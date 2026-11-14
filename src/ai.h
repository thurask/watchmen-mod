// ai.h - Watchmen Menu 0.2.0-preview6, ai_heroes group: the pure parts (no game memory, no Windows calls), so test_host/ai_test.cpp can
// check every decision on its own (s20/research_ai_heroes.md). The game side (ai_game.h) fills the small input structs from
// memory and acts on the answers.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "ai_anim_table.h"

namespace ai {

// ---------------------------------------------------------------- animation classes (data, ai_anim_table.h)
static inline const ClassInfo *class_info(int32_t class_id)
{
	for (int i = 0; i < kClassCount; ++i)
		if (kClasses[i].class_id == class_id)
			return &kClasses[i];
	return nullptr;
}
static inline bool class_has_id(int32_t class_id, int32_t state_id)
{
	const ClassInfo *c = class_info(class_id);
	if (!c)
		return false;
	for (int i = 0; i < c->nids; ++i)
		if (c->ids[i].id == state_id)
			return true;
	return false;
}
// the body classes of the heroes (a face class 7 / 8 / 11 never gets the hero speed)
static inline bool hero_body_class(int32_t class_id) { return class_id == 0 || class_id == 1; }
static inline const LevelInfo *level_info(int32_t scene_id)
{
	for (int i = 0; i < kLevelCount; ++i)
		if (kLevels[i].scene_id == scene_id)
			return &kLevels[i];
	return nullptr;
}

// ---------------------------------------------------------------- dance: moves with a state id (command_force_anim_always)
struct Move { const char *label; int32_t id; };
constexpr int32_t kMixed = -2;
// 0.2.0-preview25: the three random choices: per enemy, a new pick each time its move ends
constexpr int32_t kRandAny = -3, kRandDance = -4, kRandFidget = -5;
static inline bool random_choice(int32_t c) { return c == kRandAny || c == kRandDance || c == kRandFidget; }
// the dropdown: "Mixed" first, then every move that some Part 2 class has
static const Move kMoves[] = {
	{ "Mixed (each enemy picks one of its own)", kMixed },
	{ "Random: any move, a new one each time (per enemy)", kRandAny },
	{ "Random cage dance, a new one each time (per enemy; Bordello data with the dances)", kRandDance },
	{ "Random idle / fidget, a new one each time (per enemy; Bordello data with the fidgets)", kRandFidget },
	{ "Beckon (every class)", 70 },
	{ "Fighting stance (combat idle)", 9 },
	{ "Twilight taunt A (dominatrices, Twilight Lady)", 59 },
	{ "Twilight taunt B (dominatrices, Twilight Lady)", 60 },
	{ "Twilight taunt C (dominatrices, Twilight Lady)", 61 },
	{ "Twilight taunt D (dominatrices, Twilight Lady)", 62 },
	{ "Twilight taunt E (dominatrices, Twilight Lady)", 63 },
	// 0.2.0-preview23: the NightClub cage dances, states 64 .. 66 of the Enemy04 class in the variant test 5 data (its manifest says
	// dance_states=64,65,66); without that data in the running Bordello level they fall back to Beckon (dance_pick)
	{ "Cage dance C, 88 s (dominatrices; Bordello data with the dances)", 64 },
	{ "Cage dance D, 30 s (dominatrices; Bordello data with the dances)", 65 },
	{ "Cage dance B, 22 s (dominatrices; Bordello data with the dances)", 66 },
};
constexpr int32_t kDanceFirst = 64, kDanceLast = 66; // 0.2.0-preview23: states that exist only with the dance data
static inline bool data_dance(int32_t id) { return id >= kDanceFirst && id <= kDanceLast; }
// 0.2.0-preview25: the Enemy04 idle / fidget / gesture states of the variant test 5 data (manifest fidget_states=90-115; build_vt5.py
// FIDGETS: COM idle_fidget A-D, idle_gesture A-D, EXP idle_fidget A-C, idle_var A-D fidgets A-C, idle_var_E fidget A-C)
constexpr int32_t kFidgetFirst = 90, kFidgetLast = 115;
static inline bool data_fidget(int32_t id) { return id >= kFidgetFirst && id <= kFidgetLast; }
constexpr int kMoveCount = (int)(sizeof(kMoves) / sizeof(kMoves[0]));
// a class's own dance list (research 2.2): class 10 the five Twilight taunts and Beckon (0.2.0-preview23: and the three cage dances
// when the running level's data has them), 3 / 5 Beckon and the fighting stance, heroes Beckon
static inline int class_moves(int32_t class_id, int32_t out[12], bool dances = false)
{
	int n = 0;
	if (class_id == 10)
	{
		for (int32_t id = 59; id <= 63; ++id)
			out[n++] = id;
		out[n++] = 70;
		if (dances)
			for (int32_t id = kDanceFirst; id <= kDanceLast; ++id)
				out[n++] = id;
	}
	else if (class_id == 3 || class_id == 5)
		out[n++] = 70, out[n++] = 9;
	else if (class_id == 0 || class_id == 1)
		out[n++] = 70;
	return n;
}
// the state id one dancer gets: Mixed = one of its class's own moves (by seed); a move its class lacks = Beckon (70, every class
// has it [data]); -1 = nothing to play (unknown class)
static inline int32_t dance_pick(int32_t choice, int32_t class_id, uint32_t seed, bool dances = false)
{
	int32_t own[12];
	const int n = class_moves(class_id, own, dances);
	if (n <= 0)
		return -1;
	if (choice == kMixed)
		return own[seed % (uint32_t)n];
	for (int i = 0; i < n; ++i)
		if (own[i] == choice)
			return choice;
	return !data_dance(choice) && class_has_id(class_id, choice) ? choice : 70;
}
static inline const char *move_label(int32_t id)
{
	for (const Move &m : kMoves)
		if (m.id == id)
			return m.label;
	return data_fidget(id) ? "Idle / fidget (Bordello data)" : "?";
}
// 0.2.0-preview25: the states one random choice draws from for a class. Any = its own moves (taunts, Beckon, the cage dances with the
// data), the fighting stance where the class has it, and the fidgets with the data (class 10 only); Dance = the cage dances (Beckon
// without the data); Fidget = the fidgets (class 10 with the data), else the fighting stance, else Beckon. 0 = nothing (unknown class)
static inline int random_pool(int32_t choice, int32_t class_id, bool dances, bool fidgets, int32_t out[48])
{
	int n = 0;
	if (choice == kRandAny)
	{
		int32_t own[12];
		const int k = class_moves(class_id, own, dances);
		for (int i = 0; i < k; ++i)
			out[n++] = own[i];
		bool has9 = false;
		for (int i = 0; i < k; ++i)
			has9 |= own[i] == 9;
		if (n && !has9 && class_has_id(class_id, 9))
			out[n++] = 9;
		if (n && fidgets && class_id == 10)
			for (int32_t id = kFidgetFirst; id <= kFidgetLast; ++id)
				out[n++] = id;
	}
	else if (choice == kRandDance)
	{
		if (class_id == 10 && dances)
			for (int32_t id = kDanceFirst; id <= kDanceLast; ++id)
				out[n++] = id;
		else if (class_info(class_id))
			out[n++] = 70;
	}
	else if (choice == kRandFidget)
	{
		if (class_id == 10 && fidgets)
			for (int32_t id = kFidgetFirst; id <= kFidgetLast; ++id)
				out[n++] = id;
		else if (class_has_id(class_id, 9))
			out[n++] = 9;
		else if (class_info(class_id))
			out[n++] = 70;
	}
	return n;
}
// one pick from the pool by seed, not the previous one when there is another; -1 = nothing to play
static inline int32_t random_pick(int32_t choice, int32_t class_id, uint32_t seed, int32_t prev, bool dances, bool fidgets)
{
	int32_t pool[48];
	const int n = random_pool(choice, class_id, dances, fidgets, pool);
	if (n <= 0)
		return -1;
	seed ^= seed >> 16; seed *= 0x7FEB352Du; seed ^= seed >> 15; seed *= 0x846CA68Bu; seed ^= seed >> 16; // a well-mixed hash of the seed
	int32_t id = pool[seed % (uint32_t)n];
	if (id == prev && n > 1)
		id = pool[(seed % (uint32_t)n + 1 + (seed >> 8) % (uint32_t)(n - 1)) % (uint32_t)n];
	return id;
}
// how long a random pick may hold before the next one when the state never ends by itself (the fighting stance and Beckon loop): 8 s;
// the others end on their own (taunts, dances, fidgets step out at 90 %), with 120 s as a safety net
static inline uint32_t random_hold_ms(int32_t id) { return id == 9 || id == 70 ? 8000u : 120000u; }
// re-force only when the dancer stands (physics state 0), lives, and plays something else
static inline bool dance_needs_force(int32_t cur_state_id, int32_t want, int32_t phys_state, float health)
{
	return want >= 0 && phys_state == 0 && health > 0.0f && cur_state_id != want;
}

// ---------------------------------------------------------------- practice: which enemies become dummies (research 1.3)
struct PrIn
{
	bool eligible;      // hk_eligible: CharacterRoot, not playable, no player ctrl, not 25 / 35
	float health;
	int32_t placeholder;
	bool enemy_root;    // the active root behaviour derives from Enemy (class id 364)
	int32_t forced;     // the Enemy's forced state (0 none)
	bool slave;         // AnimationCtrl _eslaveof != 0 (paired move)
	int32_t phys;       // CharacterPhysics state
};
enum PrOut { PR_SKIP = 0, PR_TRACK, PR_SCRIPT, PR_BUSY };
static inline PrOut practice_classify(const PrIn &p)
{
	if (!p.eligible || !(p.health > 0.0f) || p.placeholder != 0)
		return PR_SKIP;
	if (!p.enemy_root || p.forced != 0)
		return PR_SCRIPT;
	if (p.slave || (p.phys != 0 && p.phys != 1))
		return PR_BUSY;
	return PR_TRACK;
}
// build 9: the game's AI pause has no flag of its own. BehaviorHandler.command_set_pause(t) 0x618f33 sets 'enabled' = !t on the
// active root behaviour and on every Node below it, so an enemy is paused when that root's own enabled byte (Node +0x54) is 0
// [code]. One the game had paused before practice took it (a level script's set_pause(1), the brainless auto-target state) is
// left paused when practice lets it go.
static inline bool already_paused(bool has_root, uint8_t root_enabled) { return has_root && root_enabled == 0; }

// ---------------------------------------------------------------- clear room (research 3.2)
struct ClearIn
{
	bool eligible, versus_opponent, alive, placeholder;
	int32_t invulnerable, damage_state;
	float min_health;   // the level's value (a practice dummy's saved one)
	bool in_range;
	bool slave;
	int32_t phys;
};
enum ClearOut { CL_SKIP = 0, CL_KNOCK, CL_KEPT, CL_PROT, CL_BUSY, CL_FAR };
static inline ClearOut clear_classify(const ClearIn &c)
{
	if (!c.eligible || c.versus_opponent || !c.alive || c.placeholder)
		return CL_SKIP;
	if (!c.in_range)
		return CL_FAR;
	if (c.invulnerable != 0 || c.damage_state == 1)
		return CL_PROT;
	if (c.min_health > 0.0f)
		return CL_KEPT;
	if (c.slave || c.phys == 3)
		return CL_BUSY;
	return CL_KNOCK;
}
constexpr float kKillDamage = 100000.0f;
constexpr int kClearPerFrame = 24;
constexpr unsigned kClearRetryMs = 3000;

// ---------------------------------------------------------------- hero speed (research 4)
constexpr float kSpeedMin = 0.5f, kSpeedMax = 1.5f;
static inline float speed_clamp(float f) { return !(f == f) ? 1.0f : f < kSpeedMin ? kSpeedMin : f > kSpeedMax ? kSpeedMax : f; }
static inline float speed_target(float orig, float factor) { return orig * speed_clamp(factor); }
static inline bool speed_needs_write(float cur, float target) { return !(fabsf(cur - target) <= 1e-4f); }
static inline bool speed_orig_sane(float v) { return v == v && v > 0.05f && v < 5.0f; }

// ---------------------------------------------------------------- swap heroes (research 5)
// PlayerManager's control list: index 0 Rorschach, 1 Nite Owl (command_game_event 1)
static inline int ctrl_index_for_type(int32_t type) { return type == 0 ? 0 : type == 1 ? 1 : -1; }
static inline const char *hero_name(int32_t type) { return type == 0 ? "Rorschach" : type == 1 ? "Nite Owl" : "?"; }
struct SwapIn
{
	int game_mode;
	bool loading, level_ok, photo;
	int32_t pvp;            // PlayerManager +0x14
	bool both_found;
	float health[2];
	int32_t phys[2];
	bool locked[2], slave[2];
	float dist;             // between the heroes (-1 unknown)
	bool busy;              // a swap step is running
};
static inline const char *swap_refusal(const SwapIn &s)
{
	if (s.busy)
		return "a swap is already running";
	if (!s.level_ok || s.loading)
		return "no level is running";
	if (s.photo)
		return "photo mode is on";
	if (s.game_mode != 1 && s.game_mode != 2)
		return s.game_mode == 3 ? "co-op: both heroes are players already" : "single player only";
	if (s.pvp != 0)
		return "the versus fight has begun";
	if (!s.both_found)
		return "both heroes must be in the level";
	for (int i = 0; i < 2; ++i)
	{
		if (!(s.health[i] > 0.0f))
			return "both heroes must be alive";
		if (s.phys[i] != 0 && s.phys[i] != 1)
			return "a hero is busy (ragdoll, finisher / climb animation or charge)";
		if (s.locked[i])
			return "a cutscene or scripted sequence holds the player";
		if (s.slave[i])
			return "a hero is in a paired move";
	}
	if (!(s.dist >= 0.0f) || s.dist > 30.0f)
		return "bring your partner closer (Teleport: partner next to me) - he must be within 30 m";
	return nullptr;
}
constexpr unsigned kSwapTimeoutMs = 1000;

// ---------------------------------------------------------------- weapons (research 6)
struct WeaponLine { int32_t scene_id; const char *carriers, *weapons; };
static const WeaponLine kWeapons[] = {
	{ 7, "Heavies (1H x30, 2H x16)", "1H: bottle (breaks). 2H: baseball bat, monkey wrench" },
	{ 8, "Thugs and fast thugs (1H x29, 2H x14)", "1H: bottle (breaks), nail board, 2x4 torch. 2H: wood board, street sign, 2x4 torch, nail board, barbed piping" },
	{ 8, "Big thugs (1H x5, 2H x9)", "1H: bottle, army knife, 2x4. 2H: as the thugs" },
	{ 9, "Dominatrices (1H x24)", "1H: police baton, paddle (both one-handed for the player)" },
	{ 9, "Gimps (1H x9, 2H x11)", "1H: army knife, paddle, 2x4. 2H: mace, 2x4" },
};
constexpr int kWeaponLineCount = (int)(sizeof(kWeapons) / sizeof(kWeapons[0]));
constexpr float kTakeRange = 4.0f;
// drop = the request is "Drop weapon": dropping is fine while Rorschach moves (physics state != 0), so only the "busy" test is
// waived for it; a paired move and a cutscene / scripted hold refuse a drop as they refuse a take
static inline const char *weapon_refusal(int32_t hero_type, int32_t phys, bool slave, bool locked, bool drop = false)
{
	if (hero_type == 1)
		return "Nite Owl has no weapon moves in this game";
	if (hero_type != 0)
		return "no human-controlled Rorschach";
	if (phys != 0 && !drop)
		return "Rorschach is busy (in the air, ragdoll, animation or charge)";
	if (slave)
		return "Rorschach is in a paired move";
	if (locked)
		return "a cutscene or scripted sequence holds the player";
	return nullptr;
}

// ---------------------------------------------------------------- camera scenes (research 7.1) [data: level meta r7]
struct TourCount { int32_t scene_id; int tours, unskippable; };
static const TourCount kTours[] = { { 7, 62, 34 }, { 8, 51, 13 }, { 9, 98, 75 }, { 30, 2, 2 } };
static inline const TourCount *tours_of(int32_t scene_id)
{
	for (const TourCount &t : kTours)
		if (t.scene_id == scene_id)
			return &t;
	return nullptr;
}

// ---------------------------------------------------------------- session stats (research 8)
// best hit chain: hits by the human hero on enemies, each within 'gap' frames of the previous one; a real hit taken breaks it
struct Chain { long cur, best; uint32_t last; bool any; };
static inline void chain_hit(Chain &c, uint32_t frame, uint32_t gap)
{
	if (c.any && frame - c.last <= gap)
		++c.cur;
	else
		c.cur = 1;
	c.any = true;
	c.last = frame;
	if (c.cur > c.best)
		c.best = c.cur;
}
static inline void chain_break(Chain &c) { c.cur = 0; c.any = false; }
// 3.0 s of game time in frames at the current game frame time (clamped 10 .. 2000 frames)
static inline uint32_t chain_gap_frames(float game_dt)
{
	if (!(game_dt > 0.0f) || game_dt > 1.0f)
		return 180;
	float f = ceilf(3.0f / game_dt);
	if (f < 10.0f)
		f = 10.0f;
	if (f > 2000.0f)
		f = 2000.0f;
	return (uint32_t)f;
}
// _ilastspecialaction at a finishing-move log: 3 finisher, 0x1D stomp (KILL_PRONE_TARGET), anything else "other"
enum FinKind { FIN_OTHER = 0, FIN_FINISHER, FIN_STOMP };
static inline FinKind finisher_kind(int32_t last_special) { return last_special == 3 ? FIN_FINISHER : last_special == 0x1D ? FIN_STOMP : FIN_OTHER; }
// the victim's animation state at a hit (ANIMATION_STATE ids): COUNTER_ATTACK_VICTIM_xx / FINISH_MOVE_VICTIM_xx (probe PA4 checks
// whether the victim is already in that state when the hit lands)
static inline bool counter_victim_state(int32_t id)
{
	return id == 10 || (id >= 27 && id <= 32) || id == 55 || id == 57 || id == 71 || id == 72 || id == 81;
}
static inline bool finish_victim_state(int32_t id)
{
	return id == 8 || (id >= 33 && id <= 38) || id == 56 || id == 79 || id == 80 || id == 82 || id == 83;
}

// ---------------------------------------------------------------- probes: the first line of every ai_ probe file
static inline int probe_first_line(char *out, size_t n, const char *version, const char *name, const char *local_time, uint32_t frame, int32_t scene)
{
	return snprintf(out, n, "watchmen_menu %s probe ai_%s v1 %s frame %u level %d", version, name, local_time, (unsigned)frame, (int)scene);
}

} // namespace ai
